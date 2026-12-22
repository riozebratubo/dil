"""The blend modes that read the backdrop -- GLSL (shared),
HLSL, the built-in list, and the fxc entry."""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from patchlib import patch  # noqa: E402

GLSL = r'''
// A layer drawn back over a copy of what is under it, mixed by a blend mode
// that needs the backdrop (layer.blendMode). Drawn with blending
// off: it writes the finished pixel. uTex is the layer, uTex1 the backdrop
// copy (both premultiplied), and
//   uP0 = (the mode, as BlendMode's number, 0, 0, 0)
//   uP1, uP2 = the backdrop's uv from the layer's: (m00, m01, m10, m11) and
//          (tx, ty), an affine map the backend works out from the quad
// The formulas are the W3C compositing spec's, source-over.
constexpr const char kBlendShader[] =
    "highp float dil_lum(highp vec3 c) { return dot(c, vec3(0.3, 0.59, 0.11)); }\n"
    "highp vec3 dil_clip_color(highp vec3 c)\n"
    "{\n"
    "    highp float l = dil_lum(c);\n"
    "    highp float n = min(min(c.r, c.g), c.b);\n"
    "    highp float x = max(max(c.r, c.g), c.b);\n"
    "    if (n < 0.0)\n"
    "    {\n"
    "        c = vec3(l, l, l) + (c - vec3(l, l, l)) * l / max(l - n, 0.00001);\n"
    "    }\n"
    "    if (x > 1.0)\n"
    "    {\n"
    "        c = vec3(l, l, l) + (c - vec3(l, l, l)) * (1.0 - l) / max(x - l, 0.00001);\n"
    "    }\n"
    "    return c;\n"
    "}\n"
    "highp vec3 dil_set_lum(highp vec3 c, highp float l)\n"
    "{\n"
    "    highp float d = l - dil_lum(c);\n"
    "    return dil_clip_color(c + vec3(d, d, d));\n"
    "}\n"
    "highp float dil_sat(highp vec3 c) { return max(max(c.r, c.g), c.b) - min(min(c.r, c.g), c.b); }\n"
    "highp vec3 dil_set_sat(highp vec3 c, highp float s)\n"
    "{\n"
    "    highp float n = min(min(c.r, c.g), c.b);\n"
    "    highp float x = max(max(c.r, c.g), c.b);\n"
    "    highp vec3  r = vec3(0.0, 0.0, 0.0);\n"
    "    if (x > n)\n"
    "    {\n"
    "        r = (c - vec3(n, n, n)) * s / (x - n);\n"
    "    }\n"
    "    return r;\n"
    "}\n"
    "highp float dil_soft(highp float s, highp float d)\n"
    "{\n"
    "    highp float dd = d <= 0.25 ? ((16.0 * d - 12.0) * d + 4.0) * d : sqrt(d);\n"
    "    return s <= 0.5 ? d - (1.0 - 2.0 * s) * d * (1.0 - d) : d + (2.0 * s - 1.0) * (dd - d);\n"
    "}\n"
    "highp float dil_hard(highp float s, highp float d)\n"
    "{\n"
    "    return s <= 0.5 ? 2.0 * s * d : 1.0 - 2.0 * (1.0 - s) * (1.0 - d);\n"
    "}\n"
    "highp float dil_dodge(highp float s, highp float d)\n"
    "{\n"
    "    highp float r = 1.0;\n"
    "    if (d <= 0.0)\n"
    "    {\n"
    "        r = 0.0;\n"
    "    }\n"
    "    else if (s < 1.0)\n"
    "    {\n"
    "        r = min(1.0, d / (1.0 - s));\n"
    "    }\n"
    "    return r;\n"
    "}\n"
    "highp float dil_burn(highp float s, highp float d)\n"
    "{\n"
    "    highp float r = 0.0;\n"
    "    if (d >= 1.0)\n"
    "    {\n"
    "        r = 1.0;\n"
    "    }\n"
    "    else if (s > 0.0)\n"
    "    {\n"
    "        r = 1.0 - min(1.0, (1.0 - d) / s);\n"
    "    }\n"
    "    return r;\n"
    "}\n"
    "highp vec3 dil_blend(highp float m, highp vec3 s, highp vec3 d)\n"
    "{\n"
    "    highp vec3 b = s;\n"
    "    if (m < 4.5)\n"
    "    {\n"
    "        b = min(s, d);\n"
    "    }\n"
    "    else if (m < 6.5)\n"
    "    {\n"
    "        b = vec3(dil_hard(d.r, s.r), dil_hard(d.g, s.g), dil_hard(d.b, s.b));\n"
    "    }\n"
    "    else if (m < 7.5)\n"
    "    {\n"
    "        b = vec3(dil_soft(s.r, d.r), dil_soft(s.g, d.g), dil_soft(s.b, d.b));\n"
    "    }\n"
    "    else if (m < 8.5)\n"
    "    {\n"
    "        b = vec3(dil_hard(s.r, d.r), dil_hard(s.g, d.g), dil_hard(s.b, d.b));\n"
    "    }\n"
    "    else if (m < 9.5)\n"
    "    {\n"
    "        b = vec3(dil_dodge(s.r, d.r), dil_dodge(s.g, d.g), dil_dodge(s.b, d.b));\n"
    "    }\n"
    "    else if (m < 10.5)\n"
    "    {\n"
    "        b = vec3(dil_burn(s.r, d.r), dil_burn(s.g, d.g), dil_burn(s.b, d.b));\n"
    "    }\n"
    "    else if (m < 11.5)\n"
    "    {\n"
    "        b = abs(s - d);\n"
    "    }\n"
    "    else if (m < 12.5)\n"
    "    {\n"
    "        b = s + d - 2.0 * s * d;\n"
    "    }\n"
    "    else if (m < 13.5)\n"
    "    {\n"
    "        b = dil_set_lum(dil_set_sat(s, dil_sat(d)), dil_lum(d));\n"
    "    }\n"
    "    else if (m < 14.5)\n"
    "    {\n"
    "        b = dil_set_lum(dil_set_sat(d, dil_sat(s)), dil_lum(d));\n"
    "    }\n"
    "    else if (m < 15.5)\n"
    "    {\n"
    "        b = dil_set_lum(s, dil_lum(d));\n"
    "    }\n"
    "    else\n"
    "    {\n"
    "        b = dil_set_lum(d, dil_lum(s));\n"
    "    }\n"
    "    return b;\n"
    "}\n"
    "void main()\n"
    "{\n"
    "    highp vec4 src = texture(uTex, vUV) * vCol.a;\n"
    "    highp vec2 bd  = vec2(uP1.x * vUV.x + uP1.y * vUV.y + uP2.x,\n"
    "                          uP1.z * vUV.x + uP1.w * vUV.y + uP2.y);\n"
    "    highp vec4 dst = texture(uTex1, bd);\n"
    "    highp float sa = src.a;\n"
    "    highp float da = dst.a;\n"
    "    highp vec3  sc = sa > 0.0001 ? src.rgb / sa : vec3(0.0, 0.0, 0.0);\n"
    "    highp vec3  dc = da > 0.0001 ? dst.rgb / da : vec3(0.0, 0.0, 0.0);\n"
    "    highp vec3  b  = clamp(dil_blend(uP0.x, sc, dc), 0.0, 1.0);\n"
    "    fColor = vec4((1.0 - da) * src.rgb + (1.0 - sa) * dst.rgb + sa * da * b, sa + da - sa * da);\n"
    "}\n";
'''

patch('dil/render/dil_variant_glsl.h', [
("""} // namespace variant_glsl""", GLSL.strip('\n') + """

} // namespace variant_glsl"""),
])

# BlendMode numbers: Darken 4, Overlay 6, SoftLight 7, HardLight 8, ColorDodge 9,
# ColorBurn 10, Difference 11, Exclusion 12, Hue 13, Saturation 14, Color 15,
# Luminosity 16 (dil_draw.h). The if-chain above matches them.

HLSL = r'''
// A layer drawn back over a copy of what is under it; see
// kBlendShader in dil_variant_glsl.h.
Texture2D uTex1 : register(t1);

float dil_lum(float3 c) { return dot(c, float3(0.3, 0.59, 0.11)); }
float3 dil_clip_color(float3 c)
{
    float l = dil_lum(c);
    float n = min(min(c.r, c.g), c.b);
    float x = max(max(c.r, c.g), c.b);
    if (n < 0.0)
        c = float3(l, l, l) + (c - float3(l, l, l)) * l / max(l - n, 0.00001);
    if (x > 1.0)
        c = float3(l, l, l) + (c - float3(l, l, l)) * (1.0 - l) / max(x - l, 0.00001);
    return c;
}
float3 dil_set_lum(float3 c, float l) { float d = l - dil_lum(c); return dil_clip_color(c + float3(d, d, d)); }
float  dil_sat(float3 c) { return max(max(c.r, c.g), c.b) - min(min(c.r, c.g), c.b); }
float3 dil_set_sat(float3 c, float s)
{
    float n = min(min(c.r, c.g), c.b);
    float x = max(max(c.r, c.g), c.b);
    return x > n ? (c - float3(n, n, n)) * s / (x - n) : float3(0.0, 0.0, 0.0);
}
float dil_soft(float s, float d)
{
    float dd = d <= 0.25 ? ((16.0 * d - 12.0) * d + 4.0) * d : sqrt(d);
    return s <= 0.5 ? d - (1.0 - 2.0 * s) * d * (1.0 - d) : d + (2.0 * s - 1.0) * (dd - d);
}
float dil_hard(float s, float d) { return s <= 0.5 ? 2.0 * s * d : 1.0 - 2.0 * (1.0 - s) * (1.0 - d); }
float dil_dodge(float s, float d) { return d <= 0.0 ? 0.0 : (s < 1.0 ? min(1.0, d / (1.0 - s)) : 1.0); }
float dil_burn(float s, float d) { return d >= 1.0 ? 1.0 : (s > 0.0 ? 1.0 - min(1.0, (1.0 - d) / s) : 0.0); }
float3 dil_blend(float m, float3 s, float3 d)
{
    if (m < 4.5)  return min(s, d);
    if (m < 6.5)  return float3(dil_hard(d.r, s.r), dil_hard(d.g, s.g), dil_hard(d.b, s.b));
    if (m < 7.5)  return float3(dil_soft(s.r, d.r), dil_soft(s.g, d.g), dil_soft(s.b, d.b));
    if (m < 8.5)  return float3(dil_hard(s.r, d.r), dil_hard(s.g, d.g), dil_hard(s.b, d.b));
    if (m < 9.5)  return float3(dil_dodge(s.r, d.r), dil_dodge(s.g, d.g), dil_dodge(s.b, d.b));
    if (m < 10.5) return float3(dil_burn(s.r, d.r), dil_burn(s.g, d.g), dil_burn(s.b, d.b));
    if (m < 11.5) return abs(s - d);
    if (m < 12.5) return s + d - 2.0 * s * d;
    if (m < 13.5) return dil_set_lum(dil_set_sat(s, dil_sat(d)), dil_lum(d));
    if (m < 14.5) return dil_set_lum(dil_set_sat(d, dil_sat(s)), dil_lum(d));
    if (m < 15.5) return dil_set_lum(s, dil_lum(d));
    return dil_set_lum(d, dil_lum(s));
}

float4 ps_blendshader(VSOut i) : SV_Target
{
    float4 src = uTex.Sample(uSamp, i.uv) * i.col.a;
    float2 bd  = float2(uP1.x * i.uv.x + uP1.y * i.uv.y + uP2.x, uP1.z * i.uv.x + uP1.w * i.uv.y + uP2.y);
    float4 dst = uTex1.Sample(uSamp, bd);
    float  sa  = src.a;
    float  da  = dst.a;
    float3 sc  = sa > 0.0001 ? src.rgb / sa : float3(0.0, 0.0, 0.0);
    float3 dc  = da > 0.0001 ? dst.rgb / da : float3(0.0, 0.0, 0.0);
    float3 b   = clamp(dil_blend(uP0.x, sc, dc), 0.0, 1.0);
    return float4((1.0 - da) * src.rgb + (1.0 - sa) * dst.rgb + sa * da * b, sa + da - sa * da);
}
'''

patch('dil/render/dil_d3d11.hlsl', [
("""// A layer drawn back through a rounded-rectangle mask; see kRoundClip there.""",
 HLSL.strip('\n') + """

// A layer drawn back through a rounded-rectangle mask; see kRoundClip there."""),
])

patch('dil/compiler/dil_builtin_shaders.cpp', [
("""        { "RoundClipFrag", SpirvStage::Fragment, fi + dil::variant_glsl::kRoundClip, false },""",
 """        { "RoundClipFrag", SpirvStage::Fragment, fi + dil::variant_glsl::kRoundClip, false },
        // Its second texture, the backdrop copy, at binding 3: 1 and 2 are the
        // uniform blocks. Metal reads it as [[texture(3)]].
        { "BlendShaderFrag", SpirvStage::Fragment,
          fi + "layout(binding = 3) uniform sampler2D uTex1;\\n" + dil::variant_glsl::kBlendShader, false },"""),
])

for rel, old in (('dil/CMakeLists.txt', '''                   "ps_gradient:ps_4_0:kPsGradient" "ps_roundclip:ps_4_0:kPsRoundClip")'''),
                 ('dil/preview/CMakeLists.txt', '''           "ps_gradient:ps_4_0:kPsGradient" "ps_roundclip:ps_4_0:kPsRoundClip")''')):
    patch(rel, [(old, old[:-1] + ''' "ps_blendshader:ps_4_0:kPsBlendShader")''')])
print('ok')
