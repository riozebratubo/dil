// dilc's GLSL -> HLSL translator for ShaderEffect.
//
// A `ShaderEffect { fragment { ... } }` body is GLSL ES: what the phone's
// GLES 3 compiles and what desktop GL 3.3 takes. The Direct3D 11 backend has no
// GLSL, so on a Windows build dilc translates the body to HLSL and fxc compiles
// it (dil_hlsl_build.cpp), checked against the documented subset (dil/README.md,
// "Layers and effects"): a construct outside it is an error that names it.
//
// The subset: float, int, uint, bool and their vec2..4 / ivec / uvec / bvec
// forms; arithmetic, comparison, logical and bit operators (`^^` excluded:
// HLSL has none; write `(a) != (b)`); if / for / while / do, with break and
// continue inside a loop only; functions with in, out and inout parameters;
// global and local constants; the built-ins ShaderEffect examples use
// (mix, clamp, step, smoothstep, fract, mod, floor, ceil, abs, sign, min, max,
// pow, exp, log, exp2, log2, sqrt, inversesqrt, sin, cos, tan, asin, acos,
// atan (one and two arguments), length, distance, dot, cross, normalize,
// reflect, refract, radians, degrees, and texture() of `source`);
// `dil_TexCoord0`, `fColor` (or `gl_FragColor`), and the eight numbers `u0` to
// `u7` -- none of which the shader may redeclare. Outside it: matrices,
// samplers other than `source`, uniform / varying / attribute declarations,
// arrays, structs, switch, assigning through an index (`v[0] = x`; swizzles
// assign), preprocessor lines beyond #version / #extension, gl_FragCoord, the
// vector comparison functions, textureSize and the like. One subset for every
// backend: the same front end (dil_glsl_subset.h) checks the shader here and
// for SPIR-V, in the same words.

#pragma once

#include <string>

namespace dilc {
namespace glsl {
struct EffectIface;
}
}

namespace dilc {

struct HlslResult
{
    bool        ok = false;
    std::string body;    // the translated body, without the prelude
    std::string error;   // "line 4: `mat3` is outside the ShaderEffect subset ..." when !ok
};

// Translates one `fragment { ... }` body; `iface` is its own uniforms and
// samplers, when it declares any.
HlslResult glsl_to_hlsl(const std::string& glsl, const glsl::EffectIface* iface = nullptr, bool vertex = false);

// A ShaderEffect's vertex stage as a complete HLSL program: the
// same prelude, dil_Matrix from a second constant buffer (b1), and the entry
// point `vs_custom`, which takes the vertex as the built-in one does and hands
// the pixel shader what it hands it.
std::string hlsl_vertex_program(const std::string& translated_body);

// The complete HLSL for a ShaderEffect: the prelude that declares what the
// Direct3D 11 backend binds (the same registers as dil/render/dil_d3d11.hlsl),
// the translated body, and the entry point `ps_custom`.
std::string hlsl_program(const std::string& translated_body);

// Compiles `hlsl` to a ps_4_0 bytecode with the fxc at `fxc_path`. False, with
// fxc's own message in `error`, when it does not.
bool compile_hlsl(const std::string& fxc_path, const std::string& hlsl, std::string& bytecode,
                  std::string& error, const char* profile = "ps_4_0", const char* entry = "ps_custom");

} // namespace dilc
