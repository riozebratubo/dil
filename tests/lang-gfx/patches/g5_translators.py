"""The translators take a ShaderEffect's own interface.

The effect block grows from { vec4 u[2]; float dil_Opacity; } (48 bytes) to
{ vec4 u[4]; float dil_Opacity; } (80): sixteen floats, u0..u7 the first eight.
A named uniform is n floats at its offset; a sampler of slot k is GL unit k,
D3D11 t<k>, Vulkan binding 2 + k and Metal [[texture(2 + k)]]."""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from patchlib import patch  # noqa: E402

FWD = """
namespace dilc {
namespace glsl {
struct EffectIface;
}
}
"""

# ---- SPIR-V
patch('dil/compiler/dil_spirv.h', [
("""// Translates one `fragment { ... }` body.
SpirvResult glsl_to_spirv(const std::string& glsl);""",
 """// Translates one `fragment { ... }` body; `iface` is its own uniforms and
// samplers, laid out (dil_glsl_subset.h), when it declares any.
SpirvResult glsl_to_spirv(const std::string& glsl, const glsl::EffectIface* iface = nullptr);"""),
("""#include <vector>
""", """#include <vector>
""" + FWD),
])
patch('dil/compiler/dil_spirv.cpp', [
("""SpirvResult translate(const std::string& glsl, bool builtin, SpirvStage stage)
{
    SpirvResult r;
    glsl::Options opt;
    opt.builtin       = builtin;""", """SpirvResult translate(const std::string& glsl, bool builtin, SpirvStage stage,
                      const glsl::EffectIface* iface = nullptr)
{
    SpirvResult r;
    glsl::Options opt;
    opt.builtin       = builtin;
    opt.iface         = iface;"""),
("""SpirvResult glsl_to_spirv(const std::string& glsl)
{
    return translate(glsl, false, SpirvStage::Fragment);
}""", """SpirvResult glsl_to_spirv(const std::string& glsl, const glsl::EffectIface* iface)
{
    return translate(glsl, false, SpirvStage::Fragment, iface);
}"""),
("""        case Storage::EffectU:
        {
            const uint32_t fl = ty(Type{ Base::Float, 1, false });
            const uint32_t p  = emit(OpAccessChain, m.pointer(SC_Uniform, fl),
                                     { block_var, m.const_i32(0), m.const_i32(v.index / 4), m.const_i32(v.index % 4) });
            return emit(OpLoad, fl, { p });
        }""", """        case Storage::EffectU:
        {
            const uint32_t fl = ty(Type{ Base::Float, 1, false });
            if (v.type.n == 1)
            {
                const uint32_t p = emit(OpAccessChain, m.pointer(SC_Uniform, fl),
                                        { block_var, m.const_i32(0), m.const_i32(v.index / 4), m.const_i32(v.index % 4) });
                return emit(OpLoad, fl, { p });
            }
            // A vector of the shader's own: n floats of one vec4
            // of the block, from its offset.
            const uint32_t v4 = ty(Type{ Base::Float, 4, false });
            const uint32_t p  = emit(OpAccessChain, m.pointer(SC_Uniform, v4),
                                     { block_var, m.const_i32(0), m.const_i32(v.index / 4) });
            const uint32_t whole = emit(OpLoad, v4, { p });
            if (v.type.n == 4)
                return whole;
            Words w = { whole, whole };
            for (int k = 0; k < v.type.n; ++k)
                w.push_back((uint32_t)(v.index % 4 + k));
            return emit(OpVectorShuffle, ty(v.type), w);
        }"""),
("""                put(m.globals, OpTypeArray, { arr, v4, m.const_u32(2) });
                decorate(arr, DecArrayStride, { 16 });
                const uint32_t fl = ty(Type{ Base::Float, 1, false });
                put(m.globals, OpTypeStruct, { st, arr, fl });
                member_decorate(st, 0, DecOffset, { 0 });
                member_decorate(st, 1, DecOffset, { 32 });
                block_size = 48;""", """                // Sixteen floats -- u0..u7, or the shader's own --
                // then dil_Opacity.
                put(m.globals, OpTypeArray, { arr, v4, m.const_u32(4) });
                decorate(arr, DecArrayStride, { 16 });
                const uint32_t fl = ty(Type{ Base::Float, 1, false });
                put(m.globals, OpTypeStruct, { st, arr, fl });
                member_decorate(st, 0, DecOffset, { 0 });
                member_decorate(st, 1, DecOffset, { 64 });
                block_size = 80;"""),
])

# ---- MSL
patch('dil/compiler/dil_msl.h', [
("""// Translates one `fragment { ... }` body; the entry point is `dil_effect`.
MslResult glsl_to_msl(const std::string& glsl);""",
 """// Translates one `fragment { ... }` body; the entry point is `dil_effect`.
// `iface` is its own uniforms and samplers, when it declares any.
MslResult glsl_to_msl(const std::string& glsl, const glsl::EffectIface* iface = nullptr);"""),
("""#include <vector>
""", """#include <vector>
""" + FWD),
("""    uint32_t                uniform_size = 0;   // ...and its size in bytes (48 for an effect)""",
 """    uint32_t                uniform_size = 0;   // ...and its size in bytes (80 for an effect)"""),
])
patch('dil/compiler/dil_msl.cpp', [
("""        case Storage::EffectU:
            return "U.u[" + std::to_string(v.index / 4) + "]." + "xyzw"[v.index % 4];""",
 """        case Storage::EffectU:
        {
            // n floats of one vec4 of the block, from the offset.
            std::string s = "U.u[" + std::to_string(v.index / 4) + "].";
            for (int k = 0; k < v.type.n; ++k)
                s += "xyzw"[v.index % 4 + k];
            return s;
        }"""),
("""        if (effect)
        {
            usize = 48;
            return o + "    float4 u[2];          // u0..u3, u4..u7\\n    float  dil_Opacity;\\n};\\n";
        }""", """        if (effect)
        {
            usize = 80;
            return o + "    float4 u[4];          // u0..u7, or the shader's own\\n    float  dil_Opacity;\\n};\\n";
        }"""),
("""            std::string n = "source";
            if (effect)
                env.insert(n);
            else""", """            std::string n = "source";
            if (effect && v->binding == 0)
                env.insert(n);
            else"""),
("""            if (effect)
            {
                ps.push_back("texture2d<float> source [[texture(0)]]");
                ps.push_back("sampler source_smp [[sampler(0)]]");
                ps.push_back("constant " + qual(t_u) + "& U [[buffer(0)]]");
            }""", """            if (effect)
            {
                ps.push_back("texture2d<float> source [[texture(0)]]");
                ps.push_back("sampler source_smp [[sampler(0)]]");
                ps.push_back("constant " + qual(t_u) + "& U [[buffer(0)]]");
                // The shader's own samplers: slot k at 2 + k, as Vulkan's bindings.
                for (Var* v : samplers)
                    if (v->binding != 0)
                    {
                        const std::string b = std::to_string(v->binding);
                        ps.push_back("texture2d<float> " + names.at(v) + " [[texture(" + b + ")]]");
                        ps.push_back("sampler " + names.at(v) + "_smp [[sampler(" + b + ")]]");
                    }
            }"""),
("""MslResult translate(const std::string& glsl, bool builtin, MslStage stage, const std::string& entry,
                    const std::string& ns)
{
    MslResult     r;
    glsl::Options opt;
    opt.builtin    = builtin;""", """MslResult translate(const std::string& glsl, bool builtin, MslStage stage, const std::string& entry,
                    const std::string& ns, const glsl::EffectIface* iface = nullptr)
{
    MslResult     r;
    glsl::Options opt;
    opt.builtin    = builtin;
    opt.iface      = iface;"""),
("""MslResult glsl_to_msl(const std::string& glsl)
{
    return translate(glsl, false, MslStage::Fragment, "dil_effect", "");
}""", """MslResult glsl_to_msl(const std::string& glsl, const glsl::EffectIface* iface)
{
    return translate(glsl, false, MslStage::Fragment, "dil_effect", "", iface);
}"""),
])

# ---- HLSL
patch('dil/compiler/dil_hlsl.h', [
("""// Translates one `fragment { ... }` body.
HlslResult glsl_to_hlsl(const std::string& glsl);""",
 """// Translates one `fragment { ... }` body; `iface` is its own uniforms and
// samplers, when it declares any.
HlslResult glsl_to_hlsl(const std::string& glsl, const glsl::EffectIface* iface = nullptr);"""),
("""#include <string>
""", """#include <string>
""" + FWD),
])
patch('dil/compiler/dil_hlsl.cpp', [
("""HlslResult glsl_to_hlsl(const std::string& source)
{
    HlslResult      res;
    std::vector<Tk> tk = tokenize(source);""", """HlslResult glsl_to_hlsl(const std::string& source, const glsl::EffectIface* iface)
{
    HlslResult      res;
    std::vector<Tk> tk = tokenize(source);"""),
("""        const glsl::ParseResult checked = glsl::parse(source, glsl::Options{});""",
 """        glsl::Options o;
        o.iface = iface;
        const glsl::ParseResult checked = glsl::parse(source, o);"""),
("""        // texture(source, uv) / texture2D(source, uv)
        if (w == "texture" || w == "texture2D")
        {
            const size_t open = next_real(i + 1);
            const size_t arg  = open < n ? next_real(open + 1) : n;
            const size_t comma = arg < n ? next_real(arg + 1) : n;
            out += "dil_tex(";""", """        // The shader's own numbers: n floats of the block.
        if (iface)
        {
            bool done = false;
            for (const glsl::EffectUniform& u : iface->uniforms)
                if (w == u.name)
                {
                    out += "(uU[" + std::to_string(u.offset / 4) + "].";
                    for (int k = 0; k < u.n; ++k)
                        out += "xyzw"[u.offset % 4 + k];
                    out += ")";
                    done = true;
                    break;
                }
            if (done)
                continue;
        }

        // texture(source, uv) / texture2D(source, uv)
        if (w == "texture" || w == "texture2D")
        {
            const size_t open = next_real(i + 1);
            const size_t arg  = open < n ? next_real(open + 1) : n;
            const size_t comma = arg < n ? next_real(arg + 1) : n;
            // One of the shader's own samplers is dil_tex<slot>.
            std::string fn = "dil_tex(";
            if (iface && arg < n)
                for (const glsl::EffectSampler& s : iface->samplers)
                    if (tk[arg].text == s.name)
                        fn = "dil_tex" + std::to_string(s.slot) + "(";
            out += fn;"""),
("""        "    float4 uU[2];\\n"
        "};\\n"
        "Texture2D    uTex : register(t0);\\n"
        "SamplerState uSamp : register(s0);\\n\"""", """        "    float4 uU[4];\\n"
        "};\\n"
        "Texture2D    uTex : register(t0);\\n"
        "SamplerState uSamp : register(s0);\\n"
        // A ShaderEffect's own samplers.
        "Texture2D    uTex1 : register(t1);\\n"
        "Texture2D    uTex2 : register(t2);\\n"
        "Texture2D    uTex3 : register(t3);\\n"
        "float4 dil_tex1(float2 uv) { return uTex1.SampleLevel(uSamp, uv, 0); }\\n"
        "float4 dil_tex2(float2 uv) { return uTex2.SampleLevel(uSamp, uv, 0); }\\n"
        "float4 dil_tex3(float2 uv) { return uTex3.SampleLevel(uSamp, uv, 0); }\\n\""""),
])
print('ok')
