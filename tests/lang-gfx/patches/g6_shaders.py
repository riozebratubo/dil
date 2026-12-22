"""The effect shaders that join the variants -- a colour matrix
(replacing Brightness/Contrast/Colorize and doing Saturation, Desaturate,
ColorOverlay, Gamma and MultiEffect's colour), an opacity mask, and the inner
shadow's composite. GLSL (shared), HLSL, built-in list, fxc entries; and the
three old colour shaders removed from every backend."""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from patchlib import patch  # noqa: E402

GLSL = r'''
// The colour effects as one colour matrix: Brightness, Contrast,
// Colorize, Saturation, Desaturate, ColorOverlay, Gamma and MultiEffect's
// colour, each a 3x4 matrix the CPU works out (dil_layer_fx.cpp). On straight
// colour, then clamped, then raised to 1/gamma; premultiplied in and out.
//   uP0, uP1, uP2 = the matrix's rows (r, g, b), the fourth number of each the
//                   offset; uP3.x = 1 / gamma
constexpr const char kColorMatrix[] =
    "void main()\n"
    "{\n"
    "    highp vec4 p = texture(uTex, vUV);\n"
    "    highp vec3 c = p.a > 0.0001 ? p.rgb / p.a : vec3(0.0, 0.0, 0.0);\n"
    "    highp vec4 c4 = vec4(c, 1.0);\n"
    "    highp vec3 o = clamp(vec3(dot(uP0, c4), dot(uP1, c4), dot(uP2, c4)), 0.0, 1.0);\n"
    "    o = pow(o, vec3(uP3.x, uP3.x, uP3.x));\n"
    "    fColor = vCol * vec4(o * p.a, p.a);\n"
    "}\n";

// The layer through a mask's alpha (Layer.OpacityMask,
// MultiEffect's mask). uTex1 is the mask's layer, stretched over this one.
//   uP0 = (threshold at min, spread at min, threshold at max, spread at max)
//   uP1 = (1 when inverted, 1 for the plain alpha with no thresholds, 0, 0)
constexpr const char kOpacityMask[] =
    "void main()\n"
    "{\n"
    "    highp vec4  p = texture(uTex, vUV);\n"
    "    highp float m = texture(uTex1, vUV).a;\n"
    "    if (uP1.x > 0.5)\n"
    "    {\n"
    "        m = 1.0 - m;\n"
    "    }\n"
    "    highp float k = m;\n"
    "    if (uP1.y < 0.5)\n"
    "    {\n"
    "        k = smoothstep(uP0.x - uP0.y, uP0.x + uP0.y + 0.0001, m) *\n"
    "            (1.0 - smoothstep(uP0.z - uP0.w, uP0.z + uP0.w + 0.0001, m));\n"
    "    }\n"
    "    fColor = vCol * p * k;\n"
    "}\n";

// An inner shadow's last pass: uTex is the layer blurred, uTex1
// the layer itself; the shadow is where the blurred shape, moved, does not
// reach, inside the shape.
//   uP0 = the shadow's colour, straight; uP1.xy = where it falls, in uv
constexpr const char kInnerShadow[] =
    "void main()\n"
    "{\n"
    "    highp vec4  src = texture(uTex1, vUV);\n"
    "    highp float b   = texture(uTex, vUV - uP1.xy).a;\n"
    "    highp float ia  = uP0.a * (1.0 - b);\n"
    "    fColor = vCol * vec4(src.rgb * (1.0 - ia) + uP0.rgb * ia * src.a, src.a);\n"
    "}\n";
'''

patch('dil/render/dil_variant_glsl.h', [
("""} // namespace variant_glsl""", GLSL.strip('\n') + """

} // namespace variant_glsl"""),
])

HLSL = r'''
// The colour matrix; see kColorMatrix in dil_variant_glsl.h.
float4 ps_colormatrix(VSOut i) : SV_Target
{
    float4 p  = uTex.Sample(uSamp, i.uv);
    float3 c  = straight(p);
    float4 c4 = float4(c, 1.0);
    float3 o  = clamp(float3(dot(uP0, c4), dot(uP1, c4), dot(uP2, c4)), 0.0, 1.0);
    o = pow(o, float3(uP3.x, uP3.x, uP3.x));
    return i.col * float4(o * p.a, p.a);
}

// The opacity mask; see kOpacityMask there.
float4 ps_opacitymask(VSOut i) : SV_Target
{
    float4 p = uTex.Sample(uSamp, i.uv);
    float  m = uTex1.Sample(uSamp, i.uv).a;
    if (uP1.x > 0.5)
        m = 1.0 - m;
    float k = m;
    if (uP1.y < 0.5)
        k = smoothstep(uP0.x - uP0.y, uP0.x + uP0.y + 0.0001, m) *
            (1.0 - smoothstep(uP0.z - uP0.w, uP0.z + uP0.w + 0.0001, m));
    return i.col * p * k;
}

// An inner shadow's last pass; see kInnerShadow there.
float4 ps_innershadow(VSOut i) : SV_Target
{
    float4 src = uTex1.Sample(uSamp, i.uv);
    float  b   = uTex.Sample(uSamp, i.uv - uP1.xy).a;
    float  ia  = uP0.a * (1.0 - b);
    return i.col * float4(src.rgb * (1.0 - ia) + uP0.rgb * ia * src.a, src.a);
}
'''

patch('dil/render/dil_d3d11.hlsl', [
("""// A layer drawn back through a rounded-rectangle mask; see kRoundClip there.""",
 HLSL.strip('\n') + """

// A layer drawn back through a rounded-rectangle mask; see kRoundClip there."""),
])

patch('dil/compiler/dil_builtin_shaders.cpp', [
("""        { "BlendShaderFrag", SpirvStage::Fragment,
          fi + "layout(binding = 3) uniform sampler2D uTex1;\\n" + dil::variant_glsl::kBlendShader, false },""",
 """        { "BlendShaderFrag", SpirvStage::Fragment,
          fi + "layout(binding = 3) uniform sampler2D uTex1;\\n" + dil::variant_glsl::kBlendShader, false },
        // The graphics work's effects.
        { "ColorMatrixFrag", SpirvStage::Fragment, fi + dil::variant_glsl::kColorMatrix, false },
        { "OpacityMaskFrag", SpirvStage::Fragment,
          fi + "layout(binding = 3) uniform sampler2D uTex1;\\n" + dil::variant_glsl::kOpacityMask, false },
        { "InnerShadowFrag", SpirvStage::Fragment,
          fi + "layout(binding = 3) uniform sampler2D uTex1;\\n" + dil::variant_glsl::kInnerShadow, false },"""),
])

for rel, old in (('dil/CMakeLists.txt', '''"ps_roundclip:ps_4_0:kPsRoundClip" "ps_blendshader:ps_4_0:kPsBlendShader")'''),
                 ('dil/preview/CMakeLists.txt', '''"ps_roundclip:ps_4_0:kPsRoundClip" "ps_blendshader:ps_4_0:kPsBlendShader")''')):
    patch(rel, [(old, old[:-1] + '''
                   "ps_colormatrix:ps_4_0:kPsColorMatrix" "ps_opacitymask:ps_4_0:kPsOpacityMask"
                   "ps_innershadow:ps_4_0:kPsInnerShadow")''')])
print('ok')
